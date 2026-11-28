-- ===========================================================
-- Title		:	usp_UpdateSalePrice
-- Author		:	ÀÌÃ¢¿ë / Chang-yong Lee (sibukano@ncsoft.com)
-- Create date	:	2011-07-04
-- Description	:	ÆÇ¸Å °¡°Ý °»½Å
-- ===========================================================
CREATE PROCEDURE dbo.usp_UpdateSalePrice
(
	@SaleID				BIGINT,
	@SaleType			TINYINT,
	@SellerPCID			BIGINT,
	@NewSalePrice		BIGINT,
	@NewUnitPrice		BIGINT,
	@NewBidUnitPrice	BIGINT
)
AS
BEGIN
	SET NOCOUNT, XACT_ABORT ON;
	
	DECLARE	@INIT_TRANCOUNT		INT	= @@TRANCOUNT,
			-- Error Code
			@ERR_SUCCESS		INT = 0,
			@ERR_FAILURE		INT = 1,
			@ERR_EXISTS_BID		INT = 2;
	
	BEGIN TRY
		-- Transaction validity check
		IF	(@@NESTLEVEL = 1 AND @INIT_TRANCOUNT > 0)
			RAISERROR(N'invalid initial transaction, init trancount:%d', 16, @ERR_FAILURE, @INIT_TRANCOUNT);
		
		-- Parameter validity check
		IF	(	ISNULL(@SaleID, -1) <= 0
				OR	ISNULL(@SaleType, 0) = 0
				OR	ISNULL(@SellerPCID, -1) <= 0
				OR	ISNULL(@NewSalePrice, -1) <= 0
				OR	ISNULL(@NewUnitPrice, -1) <= 0
				OR	(@SaleType = 1	AND ISNULL(@NewBidUnitPrice, -1) <= 0)
				OR	(@SaleType != 1	AND @NewBidUnitPrice IS NOT NULL)	)
			RAISERROR(N'invalid parameter, saleId:0x%I64X, saleType:%d, sellerPcId:0x%I64X, newSalePrice:%I64d, newUnitPrice:%I64d, newBidUnitPrice:%I64d', 16, @ERR_FAILURE,
											@SaleID, @SaleType, @SellerPCID, @NewSalePrice, @NewUnitPrice, @NewBidUnitPrice);
		
		IF	(@SaleType = 1)	BEGIN	-- °æ¸Å
			IF	EXISTS (
							SELECT	1
							FROM	dbo.Bid
							WHERE	SaleID		= @SaleID
							AND		BidStatus	= 2		-- ÀÔÂû Áß
						)
				RAISERROR(N'exists bid, saleId:0x%I64X', 16, @ERR_EXISTS_BID, @SaleID);
		END
		
		IF	(@INIT_TRANCOUNT = 0)
			BEGIN TRAN
		
		BEGIN
			IF	(@SaleType = 1)	BEGIN
				UPDATE	dbo.Sale
				SET		SalePrice		= @NewSalePrice,
						UnitPrice		= @NewUnitPrice,
						BidUnitPrice	= @NewBidUnitPrice
				WHERE	SaleID		= @SaleID
				AND		SaleType	= @SaleType
				AND		SellerPCID	= @SellerPCID
				AND		SaleStatus	= 2;	-- ÆÇ¸Å Áß
				IF	(@@ROWCOUNT != 1)
					RAISERROR(N'there is no such sale, saleId:0x%I64X, saleType:%d, sellerPcId:0x%I64X', 16, @ERR_FAILURE, @SaleID, @SaleType, @SellerPCID);
			END
			ELSE	BEGIN
				UPDATE	dbo.Sale
				SET		SalePrice	= @NewSalePrice,
						UnitPrice	= @NewUnitPrice
				WHERE	SaleID		= @SaleID
				AND		SaleType	= @SaleType
				AND		SellerPCID	= @SellerPCID
				AND		SaleStatus	= 2;	-- ÆÇ¸Å Áß
				IF	(@@ROWCOUNT != 1)
					RAISERROR(N'there is no such sale, saleId:0x%I64X, saleType:%d, sellerPcId:0x%I64X', 16, @ERR_FAILURE, @SaleID, @SaleType, @SellerPCID);
			END
			
			DECLARE	@ret	INT	= @ERR_FAILURE;
			EXEC @ret = dbo.usp_UpdatePriceInIndexes	@SaleID, @NewSalePrice, @NewUnitPrice;
			IF	(@ret != @ERR_SUCCESS)
				RAISERROR(N'failed to update sale price in indexes, saleId:0x%I64X, newSalePrice:%I64d, newUnitPrice:%I64d', 16, @ERR_FAILURE, @SaleID, @NewSalePrice, @NewUnitPrice);
			
			INSERT INTO	dbo.SalePriceHistory(
				SaleID,
				UpdateTime,
				SalePrice,
				UnitPrice,
				BidUnitPrice
			)
			VALUES(
				@SaleID,
				GETDATE(),
				@NewSalePrice,
				@NewUnitPrice,
				@NewBidUnitPrice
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
