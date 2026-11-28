-- ===========================================================
-- Title		:	usp_UpdateBidPrice
-- Author		:	ÀÌÃ¢¿ë / Chang-yong Lee (sibukano@ncsoft.com)
-- Create date	:	2011-07-04
-- Description	:	ÀÔÂû °¡°Ý °»½Å
-- ===========================================================
CREATE PROCEDURE dbo.usp_UpdateBidPrice
(
	@SaleID			BIGINT,
	@BidID			BIGINT,
	@BidderPCID		BIGINT,
	@NewBidPrice	BIGINT,
	@NewUnitPrice	BIGINT
)
AS
BEGIN
	SET NOCOUNT, XACT_ABORT ON;
	
	DECLARE	@INIT_TRANCOUNT		INT	= @@TRANCOUNT,
			-- Error Code
			@ERR_SUCCESS		INT = 0,
			@ERR_FAILURE		INT = 1;
	
	BEGIN TRY
		-- Transaction validity check
		IF	(@@NESTLEVEL = 1 AND @INIT_TRANCOUNT > 0)
			RAISERROR(N'invalid initial transaction, init trancount:%d', 16, @ERR_FAILURE, @INIT_TRANCOUNT);
		
		-- Parameter validity check
		IF	(	ISNULL(@SaleID, -1) <= 0
				OR	ISNULL(@BidID, -1) <= 0
				OR	ISNULL(@BidderPCID, -1) <= 0
				OR	ISNULL(@NewBidPrice, -1) <= 0
				OR	ISNULL(@NewUnitPrice, -1) <= 0	)
			RAISERROR(N'invalid parameter, saleId:0x%I64X, bidId:0x%I64X, bidderPcId:0x%I64X, newBidPrice:%I64d, newUnitPrice:%I64d', 16, @ERR_FAILURE,
											@SaleID, @BidID, @BidderPCID, @NewBidPrice, @NewUnitPrice);
		
		DECLARE	@bidData	TABLE
		(
			BidderPawnID	BIGINT			NOT NULL,
			BidderWID		SMALLINT		NOT NULL,
			BidderName		NVARCHAR(32)	NOT NULL
		);
		
		IF	(@INIT_TRANCOUNT = 0)
			BEGIN TRAN
		
		BEGIN
			UPDATE	dbo.Bid
			SET		BidPrice	= @NewBidPrice
			OUTPUT	DELETED.PawnID,
					DELETED.BidderWID,
					DELETED.BidderName
			INTO	@bidData
			WHERE	BidID		= @BidID
			AND		SaleID		= @SaleID
			AND		BidderPCID	= @BidderPCID
			AND		BidStatus	= 2;	-- ÀÔÂû Áß
			IF	(@@ROWCOUNT != 1)
				RAISERROR(N'there is no such bid, saleId:0x%I64X, bidId:0x%I64X, bidderPcId:0x%I64X', 16, @ERR_FAILURE, @SaleID, @BidID, @BidderPCID);
			
			UPDATE	dbo.Sale
			SET		UnitPrice		= @NewUnitPrice,
					TopBidID		= @BidID,
					TopBidderPawnID	= BidderPawnID,
					TopBidderWID	= BidderWID,
					TopBidderPCID	= @BidderPCID,
					TopBidderName	= BidderName,
					TopBidPrice		= @NewBidPrice
			FROM	@bidData
			WHERE	SaleID			= @SaleID
			AND		SaleType		= 1		-- °æ¸Å
			AND		SellerPCID		!= @BidderPCID
			AND		TopBidID		IS NOT NULL
			AND		TopBidID		!= @BidID
			AND		TopBidderPCID	IS NOT NULL
			AND		TopBidderPCID	!= @BidderPCID
			AND		TopBidPrice		IS NOT NULL
			AND		BidUnitPrice	IS NOT NULL
			AND		TopBidPrice + BidUnitPrice <= @NewBidPrice
			AND		SaleStatus		= 2;	-- ÆÇ¸Å Áß
			IF	(@@ROWCOUNT != 1)
				RAISERROR(N'there is no such sale, saleId:0x%I64X, bidId:0x%I64X, bidderPcId:0x%I64X, newBidPrice:%I64d', 16, @ERR_FAILURE, @SaleID, @BidID, @BidderPCID, @NewBidPrice);
			
			DECLARE	@ret	INT	= @ERR_FAILURE;
			EXEC @ret = dbo.usp_UpdatePriceInIndexes	@SaleID, @NewBidPrice, @NewUnitPrice;
			IF	(@ret != @ERR_SUCCESS)
				RAISERROR(N'failed to update bid price in indexes, saleId:0x%I64X, bidId:0x%I64X, newBidPrice:%I64d, newUnitPrice:%I64d', 16, @ERR_FAILURE, @SaleID, @BidID, @NewBidPrice, @NewUnitPrice);
			
			INSERT INTO dbo.BidHistory(
				SaleID,
				BidPrice,
				BidID,
				BidTime
			)
			VALUES (
				@SaleID,
				@NewBidPrice,
				@BidID,
				GETDATE()
			);
		END
		
		IF	(@INIT_TRANCOUNT = 0)
			COMMIT;
		
		RETURN	@ERR_SUCCESS;
	END TRY
	BEGIN CATCH
		IF	(XACT_STATE() != 0 AND @INIT_TRANCOUNT = 0)	BEGIN
			ROLLBACK;
			EXEC dbo.usp_LogError;
		END
		
		DECLARE	@ERR_NUMBER		INT				= ERROR_NUMBER(),
				@ERR_SEVERITY	INT				= ERROR_SEVERITY(),
				@ERR_STATE		INT				= ERROR_STATE(),
				@ERR_PROCEDURE	NVARCHAR(126)	= ERROR_PROCEDURE(),
				@ERR_MESSAGE	NVARCHAR(2048)	= ERROR_MESSAGE(),
				@ERR_CODE		INT				= @ERR_FAILURE;
		
		IF	(@ERR_NUMBER >= 50000)	BEGIN
			IF	(@ERR_PROCEDURE = OBJECT_NAME(@@PROCID))
				SET	@ERR_CODE = @ERR_STATE;
		END
		
		IF	(@@NESTLEVEL = 1)
			RAISERROR(N'[%s], %s', @ERR_SEVERITY, @ERR_CODE, @ERR_PROCEDURE, @ERR_MESSAGE);
		ELSE
			RAISERROR(@ERR_MESSAGE, @ERR_SEVERITY, @ERR_CODE);
		
		RETURN	@ERR_CODE;
	END CATCH
END
